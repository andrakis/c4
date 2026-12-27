#!/bin/bash
# test-ce-remote -- tools/ce/ce-remote-check.mjs, the check of a running
# code engine from this host (docs/codeengine.md, "Deploying"), against
# tools/ce/ce-serve.mjs on this host: the page, and ceapi (the native c4sp)
# over a store of the 64-bit disk's programs. Given the store as a folder
# and as a tar: OK. Then what it must catch: another store's builds, a page
# file not the tree's, nothing at the address (each FAILED, exit 1), and a
# bad call or a folder that is no store (exit 2).
set -u
cd "$(dirname "$0")/../.."
W=.ce-remote
fail=0
ok() { echo "  ok    $*"; }
bad() { echo "  FAIL  $*"; fail=1; }
rm -rf $W; mkdir -p $W/work
if node tools/ce/ce-import.mjs -q --images .c4pc/disk64 --db $W/db --id 1 --skip-games > $W/import.out 2>&1; then
  ok "the store: $(tail -1 $W/import.out | sed 's/^ce-import: //')"
else
  bad "the store"; tail -5 $W/import.out; exit 1
fi
node tools/ce/ce-serve.mjs $W/db 0 > $W/serve.out 2>&1 &
srv=$!
k=0
while [ $k -lt 100 ] && ! grep -q '^ce-serve: http' $W/serve.out; do sleep 0.1; k=$((k + 1)); done
port=$(sed -n 's|^ce-serve: http://localhost:\([0-9]*\)/.*|\1|p' $W/serve.out)
[ -n "$port" ] || { bad "ce-serve did not start: $(cat $W/serve.out)"; kill $srv 2> /dev/null; exit 1; }
# check NAME WANT-EXIT GREP ARGS...: ce-remote-check ARGS ended WANT-EXIT, its output has GREP
check() {
  local name=$1 want=$2 pat=$3 r
  shift 3
  node tools/ce/ce-remote-check.mjs "$@" > $W/$name.out 2>&1
  r=$?
  if [ $r = $want ] && grep -q -- "$pat" $W/$name.out; then return 0; fi
  bad "$name: exit $r (wanted $want), output:"; sed 's/^/        /' $W/$name.out | head -12
  return 1
}
check folder 0 '^ce-remote-check: OK' 127.0.0.1:$port $W/db \
  && ok "a folder: $(grep -c '^  ok' $W/folder.out) checks, $(sed -n 's/^  ok    build 1: \([0-9]*\) requests.*/\1/p' $W/folder.out) requests, each the oracle's ($(sed -n 's/^ce-remote-check: OK (.*, \(.*\))$/\1/p' $W/folder.out))"
grep -q '^  ok    the page: /ce/ and 4 files' $W/folder.out || bad "the page was not asked: $(grep page $W/folder.out)"
tar --format=ustar -cf $W/store.tar -C $W/db MANIFEST snap
check tar 0 '^ce-remote-check: OK' http://127.0.0.1:$port/ $W/store.tar --every 10 --work $W/work \
  && ok "the store's tar (every 10th request), unpacked under --work and removed after: $(ls -A $W/work | wc -l) left"
[ -z "$(ls -A $W/work)" ] || bad "--work not emptied: $(ls -A $W/work)"
# another store: build 1 made from another commit
cp -r $W/db $W/db2
sed -i 's/^rev: .*/rev: 0000000000000000000000000000000000000000/' $W/db2/snap/1/build.txt
check other 1 '^  FAIL  /api/builds: not the oracle' 127.0.0.1:$port $W/db2 --every 25 \
  && ok "another store's build 1 (its rev): /api/builds FAILED, though --every 25 asks no BUILDS of the list"
# a page file not the tree's
cp -r src/c4ix/ce/www $W/www
echo '/* changed */' >> $W/www/ce.css
check www 1 '^  FAIL  /ce/ce.css: ' 127.0.0.1:$port $W/db --www $W/www --every 50 \
  && ok "a page file not the tree's: /ce/ce.css FAILED"
kill $srv 2> /dev/null
wait $srv 2> /dev/null
# nothing there (ce-serve gone): at once, nothing more asked
t0=$(date +%s)
check none 1 'nothing answers at http://127.0.0.1' 127.0.0.1:$port $W/db \
  && ok "nothing at the address: FAILED in $(( $(date +%s) - t0 )) s, $(grep -c '^  FAIL' $W/none.out) FAIL line"
check usage 2 'usage:' 127.0.0.1:$port && ok "no store named: exit 2"
check nostore 2 'not a store' 127.0.0.1:$port $W/www && ok "a folder that is no store: exit 2"
[ $fail = 0 ] && rm -rf $W
[ $fail = 0 ] && echo "test-ce-remote: OK" || { echo "test-ce-remote: FAILED ($W)"; exit 1; }
