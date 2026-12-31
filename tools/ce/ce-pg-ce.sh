#!/bin/ash
# ce-pg-ce.sh -- run by C4IX's ash as root in test-ce-pg64, after ce-pg-run.sh has stopped its
# own PostgreSQL (plan-cepg P4): ce's way to PostgreSQL, as a machine like Cyron's db uses it.
# The package's place, /usr/pgsql, is the test's tree (/mnt/a/pg); this build's ce and cedb are
# put in /bin; /var/ce/db is the test's store. ce pg init makes a cluster of its own in
# /var/ce/pg. Every line for the host starts CEP.
ln -s /mnt/a/pg /usr/pgsql
cp /mnt/a/ce.c4r /bin/ce; cp /mnt/a/cedb.c4r /bin/cedb
mkdir /var/ce 2>/dev/null
ln -s /mnt/a/db /var/ce/db
ce init > /tmp/cep.out 2>&1
echo "CEP init rc=$?"
ce pg 2>&1 | sed 's/^/CEP state0: /'
t0=$(date +%s)
ce pg init > /tmp/cep.out 2>&1
echo "CEP pginit rc=$? $(( $(date +%s) - t0 )) s"
sed 's/^/CEP pginit: /' /tmp/cep.out
ce pg 2>&1 | sed 's/^/CEP state1: /'
ls -l /var/ce | sed 's/^/CEP ls: /'
t0=$(date +%s)
ce pg load 1 > /tmp/cep.out 2>&1
echo "CEP load rc=$? $(( $(date +%s) - t0 )) s"
tail -2 /tmp/cep.out | sed 's/^/CEP load: /'
ce pg load 1 > /tmp/cep.out 2>&1
echo "CEP again rc=$? $(grep -c 'never rewritten' /tmp/cep.out)"
ce pg init > /tmp/cep.out 2>&1
echo "CEP reinit rc=$?"
sed 's/^/CEP reinit: /' /tmp/cep.out
ce pg 2>&1 | sed 's/^/CEP state2: /'
# as after a boot: /var/log is in RAM, so PostgreSQL's log directory is gone (ce makes it again)
ce pg stop > /dev/null 2>&1; rm -r /var/log/postgres
ce on --roles db --backend pg > /tmp/cep.out 2>&1
echo "CEP on rc=$?"
sed 's/^/CEP on: /' /tmp/cep.out
# cedb takes its port once its connection to PostgreSQL is made: asked until it answers
t0=$(date +%s); n=0
while [ $n -lt 30 ]; do
  echo PING | nc -w 3 127.0.0.1 7070 > /tmp/cep.ping 2>/dev/null
  grep -q '"cedb"' /tmp/cep.ping && break
  sleep 2; n=$((n + 1))
done
echo "CEP wait $(( $(date +%s) - t0 )) s"
# (an answer ends with no newline: one put after it)
{ cat /tmp/cep.ping; echo; } | sed 's/^/CEP ping: /'
{ echo "IMAGES build=1 count=1" | nc -w 3 127.0.0.1 7070; echo; } | sed 's/^/CEP images: /'
grep -E '^(backend|pg) ' /var/ce/ce.conf | sed 's/^/CEP conf: /'
grep '^ce ' /etc/rc | sed 's/^/CEP rc: /'
ce stop > /tmp/cep.out 2>&1
echo "CEP stop rc=$?"
sed 's/^/CEP stop: /' /tmp/cep.out
ce pg 2>&1 | sed 's/^/CEP state3: /'
ce off > /tmp/cep.out 2>&1
echo "CEP off rc=$?"
