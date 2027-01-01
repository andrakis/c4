#!/bin/ash
# ce-pg-run.sh -- run by C4IX's ash as root from test-ce-pg's disk (plan-cepg): PostgreSQL
# from /mnt/a/pg (bin, share, lib), started as the port's own test starts it
# (ports/postgres/c4/tests/pg-run.sh); a role cedb and an SQL_ASCII database ce; then
# (if there is /mnt/a/dbbad, a store with its images cut short) a load from it that fails
# in the middle of a COPY, its tables rolled back (rolled=0: not even ce_builds); then
# cedb (/mnt/a/cedb.c4r) loading the store /mnt/a/db's builds (/mnt/a/builds.txt), each
# timed, and /mnt/a/check.sql's lines (ce-pgcheck.mjs) after each step:
#   check1: every build loaded;  a load of a build there refused;
#   check2: build DROP (/mnt/a/drop.txt) dropped;  a drop of a build not there refused;
#   check3: DROP loaded again (check1's lines again)
# then (plan-cepg P3) /mnt/a/req.txt's requests (ce-dbtest.mjs --requests) answered by
# cedb -1 - twice, from PostgreSQL (-b pg) into /mnt/a/ans-pg.txt and from the store
# (ces1) into /mnt/a/ans-ces1.txt, each timed; the host compares both with the oracle.
# Every line for the host starts PG, CE or CHK.
B=/mnt/a/pg/bin
ulimit -s 4096
adduser -D -H -s /bin/ash postgres
chmod 1777 /tmp
mkdir /mnt/a/pgdata /mnt/a/pglog 2>/dev/null
chown postgres /mnt/a/pgdata /mnt/a/pglog
chmod 700 /mnt/a/pgdata
P() { su -s /bin/ash -c "export PATH=$B:/usr/busybox/mmu/bin:/usr/busybox/bin:\$PATH; $*" postgres; }
P "initdb -D /mnt/a/pgdata -U postgres --no-locale -E UTF8 --no-sync --no-instructions -c shared_buffers=16MB -c max_connections=12" > /mnt/a/pglog/initdb.out 2>&1
echo "PG initdb rc=$?"
P "pg_ctl -D /mnt/a/pgdata -l /mnt/a/pglog/pg.log -w -t 900 -o \"-c listen_addresses=127.0.0.1 -c unix_socket_directories=''\" start" > /dev/null 2>&1
echo "PG start rc=$?"
Q="-h 127.0.0.1 -U postgres"
# the package has psql but not createuser or createdb: the role and the database by SQL
P "psql $Q -d postgres -X -q -c 'CREATE ROLE cedb LOGIN' -c \"CREATE DATABASE ce OWNER cedb ENCODING 'SQL_ASCII' TEMPLATE template0 LC_COLLATE 'C' LC_CTYPE 'C'\""
echo "PG createdb rc=$?"
check() { P "psql -h 127.0.0.1 -U cedb -d ce -X -At -f /mnt/a/check.sql" 2>&1 | sed "s/^CHK /CHK $1 /"; }
# the images' and patch tables' parts (/mnt/a/part.txt: small, so that every blob has several)
PART=$(cat /mnt/a/part.txt)
# a load that fails in the middle of the blobs' COPY (/mnt/a/dbbad: the images cut short)
if [ -d /mnt/a/dbbad ]; then
  /mnt/a/cedb.c4r load 3 -D /mnt/a/dbbad --part $PART > /mnt/a/pglog/bad.out 2>&1
  rc=$?
  n=$(P "psql -h 127.0.0.1 -U cedb -d ce -X -At -c \"select count(*) from pg_tables where tablename = 'ce_builds'\"")
  echo "CE bad rc=$rc cannot=$(grep -c 'cannot be read' /mnt/a/pglog/bad.out) lost=$(grep -c 'protocol synchronization' /mnt/a/pglog/pg.log) copyfail=$(grep -c 'COPY from stdin failed' /mnt/a/pglog/pg.log) rolled=$n"
  sed 's/^/CE bad: /' /mnt/a/pglog/bad.out | tail -4
fi
for b in $(cat /mnt/a/builds.txt); do
  t0=$(date +%s)
  /mnt/a/cedb.c4r load $b -D /mnt/a/db --part $PART > /mnt/a/pglog/load$b.out 2>&1
  echo "CE load $b rc=$? $(( $(date +%s) - t0 )) s"
  sed "s/^/CE load $b: /" /mnt/a/pglog/load$b.out | tail -12
done
check 1
set -- $(cat /mnt/a/builds.txt); b=$1
/mnt/a/cedb.c4r load $b -D /mnt/a/db --part $PART > /mnt/a/pglog/again.out 2>&1
echo "CE again rc=$? $(grep -c 'never rewritten' /mnt/a/pglog/again.out)"
d=$(cat /mnt/a/drop.txt)
/mnt/a/cedb.c4r drop $d > /mnt/a/pglog/drop.out 2>&1
echo "CE drop $d rc=$?"
check 2
/mnt/a/cedb.c4r drop 99 > /mnt/a/pglog/drop99.out 2>&1
echo "CE drop99 rc=$? $(grep -c 'is not in the database' /mnt/a/pglog/drop99.out)"
/mnt/a/cedb.c4r load $d -D /mnt/a/db --part $PART > /mnt/a/pglog/reload.out 2>&1
echo "CE reload $d rc=$?"
check 3
for be in pg ces1; do
  t0=$(date +%s)
  if [ $be = pg ]; then /mnt/a/cedb.c4r -1 -b pg - < /mnt/a/req.txt > /mnt/a/ans-pg.txt 2> /mnt/a/pglog/serve-pg.err
  else /mnt/a/cedb.c4r -1 -D /mnt/a/db - < /mnt/a/req.txt > /mnt/a/ans-ces1.txt 2> /mnt/a/pglog/serve-ces1.err; fi
  echo "CE serve $be rc=$? $(( $(date +%s) - t0 )) s"
  head -3 /mnt/a/pglog/serve-$be.err | sed "s/^/CE serve $be: /"
done
P "psql -h 127.0.0.1 -U cedb -d ce -X -At -c \"select pg_database_size('ce')\"" | sed 's/^/CE size /'
du -s /mnt/a/pgdata | sed 's/^/CE du /'
free | sed 's/^/CE free /' | head -3
P "pg_ctl -D /mnt/a/pgdata -w -t 600 -m fast stop" > /dev/null 2>&1
# the server's end waited for here, a minute at most: under compat32 pg_ctl's own wait has been
# seen to give up at once ("server does not shut down"), the server ending a moment after
n=0; while [ -e /mnt/a/pgdata/postmaster.pid ] && [ $n -lt 60 ]; do sleep 1; n=$((n + 1)); done
if [ -e /mnt/a/pgdata/postmaster.pid ]; then echo "PG stop rc=1"; else echo "PG stop rc=0"; fi
tail -5 /mnt/a/pglog/pg.log | sed 's/^/PG log: /'
