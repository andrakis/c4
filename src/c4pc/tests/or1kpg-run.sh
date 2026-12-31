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
pg_ctl -D $D -w -t 600 -m fast stop > $L/stop.out 2>&1
echo "PG stop rc=$?"
t stop
sync
echo "PG done"
