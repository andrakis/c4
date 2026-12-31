#!/bin/sh
# or1kpg-run.sh -- run in Linux on OpenRISC by its console's user (vm send, from
# test-c4pc-or1kpg.sh), from its /home disk: PostgreSQL at /home/pg (make or1k-pg's
# install, relocated), its data in /home/pgdata, logs in /home/pglog. The loopback
# device up (the guest's rcS leaves it down; root's password is empty), initdb, the
# server on 127.0.0.1, psql, regression batch A (/home/or1kpg/tests.txt, as C4IX's
# test-postgres), pgbench, a stop. Each step's line starts with "PG ".
R=/home/pg
B=$R/bin
D=/home/pgdata
L=/home/pglog
export PATH=$B:$PATH LD_LIBRARY_PATH=$R/lib
ulimit -s 4096
t () { echo "PG time $1 $(date +%s)"; }
su -c '/sbin/ifconfig lo 127.0.0.1 up' root
/sbin/ifconfig lo | grep -q 'inet addr:127.0.0.1' && echo "PG lo rc=0" || echo "PG lo rc=1"
t begin
initdb -D $D -U postgres --no-locale -E UTF8 --no-instructions > $L/initdb.out 2>&1
echo "PG initdb rc=$?"
# plan-or1kpg's settings, as C4IX's (ce pg init's)
printf "shared_buffers = 16MB\nmax_connections = 12\nlisten_addresses = '127.0.0.1'\nunix_socket_directories = ''\n" >> $D/postgresql.conf
t initdb
pg_ctl -D $D -l $L/pg.log -w -t 900 start > $L/start.out 2>&1
echo "PG start rc=$?"
t start
Q="-h 127.0.0.1 -U postgres"
psql $Q -d postgres -X -At -c 'select version()' -c 'select 6 * 7' -c 'show shared_buffers' | sed 's/^/PG psql: /'
t psql
cd $L && pg_regress --inputdir=$R/share/regress --outputdir=$L/r --bindir=$B --dlpath=$R/lib \
  --host=127.0.0.1 --port=5432 --user=postgres $(cat /home/or1kpg/tests.txt) > $L/regress.out 2>&1
echo "PG regress rc=$?"
grep -E '^(ok|not ok)|tests passed|failed' $L/regress.out | sed 's/^/PG regress: /'
t regress
createdb $Q bench && pgbench $Q -i -s 1 -q bench > $L/bench-i.out 2>&1
echo "PG pgbench-init rc=$?"
t pgbench_i
pgbench $Q -c 1 -j 1 -T 20 -M simple bench > $L/bench.out 2>&1
echo "PG pgbench rc=$?"
grep -E '^tps|transactions actually processed|failed|^latency' $L/bench.out | sed 's/^/PG pgbench: /'
t pgbench
pgbench $Q -S -c 1 -j 1 -T 20 -M simple bench > $L/bench-s.out 2>&1
echo "PG pgbench-S rc=$?"
grep -E '^tps|transactions actually processed|failed|^latency' $L/bench-s.out | sed 's/^/PG pgbench-S: /'
t pgbench_S
psql $Q -d bench -X -At -c "select pg_database_size('bench')" | sed 's/^/PG size: /'
# the code engine's store (test-c4pc-or1kce, plan-or1kpg O5), as tools/ce/ce-pg-run.sh runs it
# in C4IX: /home/ce's cedb loading /home/ce/db's builds into a database ce, each step
# checked (the checks' lines to $L/chkN.txt), and its requests answered both ways into
# $L/ans-pg.txt and $L/ans-ces1.txt; every line for the host starts CE
if [ -d /home/ce ]; then
  C=/home/ce
  psql $Q -d postgres -X -q -c 'CREATE ROLE cedb LOGIN' -c "CREATE DATABASE ce OWNER cedb ENCODING 'SQL_ASCII' TEMPLATE template0 LC_COLLATE 'C' LC_CTYPE 'C'"
  echo "PG createdb rc=$?"
  check () { psql -h 127.0.0.1 -U cedb -d ce -X -At -f $C/check.sql > $L/chk$1.txt 2>&1; }
  PART=$(cat $C/part.txt)
  t ce_begin
  for b in $(cat $C/builds.txt); do
    t0=$(date +%s)
    $C/cedb load $b -D $C/db --part $PART > $L/load$b.out 2>&1
    echo "CE load $b rc=$? $(( $(date +%s) - t0 )) s"
  done
  t ce_load
  check 1
  set -- $(cat $C/builds.txt); b=$1
  $C/cedb load $b -D $C/db --part $PART > $L/again.out 2>&1
  echo "CE again rc=$? $(grep -c 'never rewritten' $L/again.out)"
  d=$(cat $C/drop.txt)
  $C/cedb drop $d > $L/drop.out 2>&1
  echo "CE drop $d rc=$?"
  check 2
  $C/cedb drop 99 > $L/drop99.out 2>&1
  echo "CE drop99 rc=$? $(grep -c 'is not in the database' $L/drop99.out)"
  $C/cedb load $d -D $C/db --part $PART > $L/reload.out 2>&1
  echo "CE reload $d rc=$?"
  check 3
  t ce_checks
  for be in pg ces1; do
    t0=$(date +%s)
    if [ $be = pg ]; then $C/cedb -1 -b pg - < $C/req.txt > $L/ans-pg.txt 2> $L/serve-pg.err
    else $C/cedb -1 -D $C/db - < $C/req.txt > $L/ans-ces1.txt 2> $L/serve-ces1.err; fi
    echo "CE serve $be rc=$? $(( $(date +%s) - t0 )) s"
    head -3 $L/serve-$be.err | sed "s/^/CE serve $be: /"
  done
  t ce_serve
  psql -h 127.0.0.1 -U cedb -d ce -X -At -c "select pg_database_size('ce')" | sed 's/^/CE size /'
  du -s $D | sed 's/^/CE du /'
fi
pg_ctl -D $D -w -t 600 -m fast stop > $L/stop.out 2>&1
echo "PG stop rc=$?"
t stop
sync
echo "PG done"
